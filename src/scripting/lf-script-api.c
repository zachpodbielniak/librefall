/*
 * lf-script-api.c - the lf.* host functions published to script mods
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every function is registered under a flat name ("lf_on") with
 * lrg_scripting_register_function(), which every backend supports; a short
 * per-language prelude then gathers them into an `lf` namespace.  Script
 * handlers are plain hook bus handlers whose user data names the script
 * function to call.
 *
 * Event representation per backend (what each libregnum bridge can carry):
 *
 *   Lua, Python, PyGObject  GObject arguments become wrapper objects that
 *                           expose LrgScriptable methods, so handlers get an
 *                           LfScriptEvent with get/set/has/fields/hook/vote/
 *                           subject/set_subject methods.
 *   crispy C, native .so    GValues are passed untouched: the LfHookEvent.
 *   Gjs (and unknown)       the bridge carries only scalars (objects arrive
 *                           as null), so handlers get the hook nick and use
 *                           lf.event_*() or ScriptApi.get_current_event().
 */

#include "librefall.h"
#include "hooks/lf-hook-event-private.h"

#include <libregnum.h>
#include <string.h>

/* consecutive failures after which a script handler is disconnected */
#define LF_SCRIPT_HANDLER_MAX_FAILURES (16)

/* how events are handed to script functions; see the file comment */
typedef enum {
	LF_SCRIPT_FLAVOR_SCALAR,
	LF_SCRIPT_FLAVOR_SCRIPTABLE,
	LF_SCRIPT_FLAVOR_NATIVE
} LfScriptFlavor;

/* which `lf` namespace prelude a backend understands */
typedef enum {
	LF_SCRIPT_PRELUDE_NONE,
	LF_SCRIPT_PRELUDE_LUA,
	LF_SCRIPT_PRELUDE_PYTHON,
	LF_SCRIPT_PRELUDE_JS
} LfScriptPrelude;

struct _LfScriptApi {
	GObject          parent_instance;

	LfHookBus       *hooks;          /* owned */
	LfConfig        *config;         /* owned */
	gchar           *owner;
	LrgScripting    *scripting;      /* weak pointer: the context owns us */
	LfScriptFlavor   flavor;
	LfHookEvent     *last_location;  /* last location/dungeon-enter (owned) */
	LfGame          *game;           /* weak pointer, from world-ready */
	GHashTable      *handler_ids;    /* ids lf.on() returned; lf.off() scope */
	gboolean         installed;
};

G_DEFINE_FINAL_TYPE(LfScriptApi, lf_script_api, G_TYPE_OBJECT)

/* the event whose script handler is running (innermost when nested) */
static LfHookEvent *current_event = NULL;

/* =========================================================================
 * LfScriptEvent: the scriptable event wrapper for Lua and Python
 * ========================================================================= */

#define LF_TYPE_SCRIPT_EVENT (lf_script_event_get_type())
G_DECLARE_FINAL_TYPE(LfScriptEvent, lf_script_event, LF, SCRIPT_EVENT, GObject)

struct _LfScriptEvent {
	GObject      parent_instance;

	LfHookEvent *event;  /* owned while the handler runs, NULL afterwards */
};

static void lf_script_event_scriptable_init(LrgScriptableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfScriptEvent, lf_script_event, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LRG_TYPE_SCRIPTABLE, lf_script_event_scriptable_init))

static void
lf_script_event_finalize(GObject *object)
{
	LfScriptEvent *self;

	self = LF_SCRIPT_EVENT(object);
	g_clear_object(&self->event);

	G_OBJECT_CLASS(lf_script_event_parent_class)->finalize(object);
}

static void
lf_script_event_class_init(LfScriptEventClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_script_event_finalize;
}

static void
lf_script_event_init(LfScriptEvent *self)
{
	self->event = NULL;
}

/*
 * A script may keep the wrapper beyond its handler; the event is dropped
 * when the handler returns so stale use fails cleanly instead of reading
 * an event the emitter already freed or reused.
 */
static LfHookEvent *
script_event_require(
	LrgScriptable  *scriptable,
	GError        **error
){
	LfScriptEvent *self;

	self = LF_SCRIPT_EVENT(scriptable);
	if (self->event == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the hook event is only valid while its handler runs");
		return NULL;
	}
	return self->event;
}

/* =========================================================================
 * GValue helpers shared by host functions and wrapper methods
 * ========================================================================= */

/* the string in @value, or NULL when it holds anything else */
static const gchar *
value_get_string(const GValue *value)
{
	if (value == NULL || !G_VALUE_HOLDS_STRING(value))
		return NULL;
	return g_value_get_string(value);
}

/* reads any integer-like or floating value as gint64 */
static gboolean
value_get_int64(
	const GValue *value,
	gint64       *out
){
	if (value == NULL || !G_IS_VALUE(value))
		return FALSE;

	switch (G_TYPE_FUNDAMENTAL(G_VALUE_TYPE(value))) {
	case G_TYPE_INT:
		*out = (gint64)g_value_get_int(value);
		return TRUE;
	case G_TYPE_UINT:
		*out = (gint64)g_value_get_uint(value);
		return TRUE;
	case G_TYPE_LONG:
		*out = (gint64)g_value_get_long(value);
		return TRUE;
	case G_TYPE_ULONG:
		*out = (gint64)g_value_get_ulong(value);
		return TRUE;
	case G_TYPE_INT64:
		*out = g_value_get_int64(value);
		return TRUE;
	case G_TYPE_UINT64:
		*out = (gint64)g_value_get_uint64(value);
		return TRUE;
	case G_TYPE_DOUBLE:
		*out = (gint64)g_value_get_double(value);
		return TRUE;
	case G_TYPE_FLOAT:
		*out = (gint64)g_value_get_float(value);
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * value_is_truthy:
 * The common ground of Lua, Python and JavaScript truthiness: false for
 * nil/None/null, FALSE, zero and the empty string; true otherwise.
 */
static gboolean
value_is_truthy(const GValue *value)
{
	gint64 number;

	if (value == NULL || !G_IS_VALUE(value))
		return FALSE;
	if (G_VALUE_HOLDS_BOOLEAN(value))
		return g_value_get_boolean(value);
	if (G_VALUE_HOLDS_STRING(value))
		return g_value_get_string(value) != NULL && g_value_get_string(value)[0] != '\0';
	if (G_VALUE_HOLDS_DOUBLE(value))
		return g_value_get_double(value) != 0.0;
	if (value_get_int64(value, &number))
		return number != 0;
	if (G_VALUE_HOLDS_OBJECT(value))
		return g_value_get_object(value) != NULL;
	if (G_VALUE_HOLDS_POINTER(value))
		return g_value_get_pointer(value) != NULL;
	return TRUE;
}

/*
 * value_to_text:
 * Renders a scalar script value the way YAML would spell it, for
 * lf.config_set() and lf.log().  Returns NULL for non-scalars.
 */
static gchar *
value_to_text(const GValue *value)
{
	gint64 number;

	if (value == NULL || !G_IS_VALUE(value))
		return NULL;
	if (G_VALUE_HOLDS_STRING(value))
		return g_strdup(g_value_get_string(value) != NULL ? g_value_get_string(value) : "");
	if (G_VALUE_HOLDS_BOOLEAN(value))
		return g_strdup(g_value_get_boolean(value) ? "true" : "false");
	if (G_VALUE_HOLDS_DOUBLE(value) || G_VALUE_HOLDS_FLOAT(value)) {
		gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];
		gdouble d;

		d = G_VALUE_HOLDS_DOUBLE(value) ? g_value_get_double(value)
		                                : (gdouble)g_value_get_float(value);
		return g_strdup(g_ascii_dtostr(buffer, sizeof(buffer), d));
	}
	if (value_get_int64(value, &number))
		return g_strdup_printf("%" G_GINT64_FORMAT, number);
	return NULL;
}

/* checks the argument count of a host function or method */
static gboolean
check_arity(
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	if (n_args >= min_args && n_args <= max_args)
		return TRUE;

	if (min_args == max_args)
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s expects %u argument(s), got %u", name, min_args, n_args);
	else
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s expects %u to %u arguments, got %u", name, min_args, max_args, n_args);
	return FALSE;
}

/* fetches a required string argument */
static const gchar *
require_string(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	const gchar *text;

	text = value_get_string(&args[index]);
	if (text == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: argument %u must be a string", name, index + 1);
	return text;
}

/* copies field @key of @event into the uninitialized @out (unset if absent) */
static void
event_get_field(
	LfHookEvent *event,
	const gchar *key,
	GValue      *out
){
	const GValue *stored;

	stored = lf_hook_event_peek_field(event, key);
	if (stored == NULL)
		return;

	/* scripts see objects as GObject, whatever their concrete type */
	if (G_VALUE_HOLDS_OBJECT(stored)) {
		g_value_init(out, G_TYPE_OBJECT);
		g_value_set_object(out, g_value_get_object(stored));
		return;
	}
	g_value_init(out, G_VALUE_TYPE(stored));
	g_value_copy(stored, out);
}

/*
 * event_set_field:
 * Stores a script value as an event field: booleans, integers, numbers,
 * strings and objects keep their type; nil removes the field.
 */
static gboolean
event_set_field(
	LfHookEvent   *event,
	const gchar   *key,
	const GValue  *value,
	GError       **error
){
	gint64 number;

	if (!G_IS_VALUE(value) ||
	    (G_VALUE_HOLDS_POINTER(value) && g_value_get_pointer(value) == NULL)) {
		lf_hook_event_set_string(event, key, NULL);
		return TRUE;
	}
	if (G_VALUE_HOLDS_STRING(value)) {
		lf_hook_event_set_string(event, key, g_value_get_string(value));
		return TRUE;
	}
	if (G_VALUE_HOLDS_BOOLEAN(value)) {
		lf_hook_event_set_boolean(event, key, g_value_get_boolean(value));
		return TRUE;
	}
	if (G_VALUE_HOLDS_DOUBLE(value) || G_VALUE_HOLDS_FLOAT(value)) {
		lf_hook_event_set_double(event, key, G_VALUE_HOLDS_DOUBLE(value)
		                         ? g_value_get_double(value)
		                         : (gdouble)g_value_get_float(value));
		return TRUE;
	}
	if (value_get_int64(value, &number)) {
		lf_hook_event_set_int(event, key, number);
		return TRUE;
	}
	if (G_VALUE_HOLDS_OBJECT(value)) {
		lf_hook_event_set_object(event, key, g_value_get_object(value));
		return TRUE;
	}

	g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
	            "cannot store a %s in event field '%s'",
	            g_type_name(G_VALUE_TYPE(value)), key);
	return FALSE;
}

/* "a,b,c" from the sorted field names */
static gchar *
event_join_fields(LfHookEvent *event)
{
	g_auto(GStrv) fields = NULL;

	fields = lf_hook_event_list_fields(event);
	return g_strjoinv(",", fields);
}

/* casts @text ("allow", "deny", "no-opinion") as the handler's vote */
static gboolean
event_vote_nick(
	LfHookEvent  *event,
	const gchar  *text,
	GError      **error
){
	gint decision;

	if (!lf_enum_from_nick(LF_TYPE_HOOK_DECISION, text, &decision)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "unknown vote '%s' (allow, deny, no-opinion)", text);
		return FALSE;
	}
	lf_hook_event_vote(event, (LfHookDecision)decision);
	return TRUE;
}

/* =========================================================================
 * LfScriptEvent methods
 * ========================================================================= */

static gboolean
method_hook(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;

	(void)args;
	if (!check_arity("event:hook", n_args, 0, 0, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	if (event == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value,
		lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(event)));
	return TRUE;
}

static gboolean
method_get(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;
	const gchar *key;

	if (!check_arity("event:get", n_args, 1, 1, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	key = event != NULL ? require_string("event:get", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	event_get_field(event, key, return_value);
	return TRUE;
}

static gboolean
method_has(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;
	const gchar *key;

	if (!check_arity("event:has", n_args, 1, 1, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	key = event != NULL ? require_string("event:has", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, lf_hook_event_has_field(event, key));
	return TRUE;
}

static gboolean
method_fields(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;

	(void)args;
	if (!check_arity("event:fields", n_args, 0, 0, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	if (event == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, event_join_fields(event));
	return TRUE;
}

static gboolean
method_set(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;
	const gchar *key;

	(void)return_value;
	if (!check_arity("event:set", n_args, 1, 2, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	key = event != NULL ? require_string("event:set", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	/* event:set(key) without a value removes the field */
	if (n_args == 1) {
		lf_hook_event_set_string(event, key, NULL);
		return TRUE;
	}
	return event_set_field(event, key, &args[1], error);
}

static gboolean
method_vote(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;
	const gchar *nick;

	(void)return_value;
	if (!check_arity("event:vote", n_args, 1, 1, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	nick = event != NULL ? require_string("event:vote", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;

	return event_vote_nick(event, nick, error);
}

static gboolean
method_subject(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;
	gpointer subject;

	(void)args;
	if (!check_arity("event:subject", n_args, 0, 0, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	if (event == NULL)
		return FALSE;

	subject = lf_hook_event_get_subject(event);
	if (subject != NULL) {
		g_value_init(return_value, G_TYPE_OBJECT);
		g_value_set_object(return_value, subject);
	}
	return TRUE;
}

static gboolean
method_set_subject(
	LrgScriptable  *scriptable,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	GError        **error
){
	LfHookEvent *event;

	(void)return_value;
	if (!check_arity("event:set_subject", n_args, 1, 1, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	if (event == NULL)
		return FALSE;

	if (G_VALUE_HOLDS_OBJECT(&args[0])) {
		lf_hook_event_set_subject(event, g_value_get_object(&args[0]));
		return TRUE;
	}
	if (G_VALUE_HOLDS_POINTER(&args[0]) && g_value_get_pointer(&args[0]) == NULL) {
		lf_hook_event_set_subject(event, NULL);
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
	            "event:set_subject expects an object or nil");
	return FALSE;
}

static const LrgScriptMethod script_event_methods[] = {
	LRG_SCRIPT_METHOD("hook", method_hook, "the hook point nick", 0),
	LRG_SCRIPT_METHOD("get", method_get, "a field's value, or nil", 1),
	LRG_SCRIPT_METHOD("has", method_has, "whether a field is set", 1),
	LRG_SCRIPT_METHOD("fields", method_fields, "comma-separated field names", 0),
	LRG_SCRIPT_METHOD("set", method_set, "set a field; nil removes it", -1),
	LRG_SCRIPT_METHOD("vote", method_vote, "vote allow / deny / no-opinion", 1),
	LRG_SCRIPT_METHOD("subject", method_subject, "the transform subject", 0),
	LRG_SCRIPT_METHOD("set_subject", method_set_subject, "replace the subject", 1),
	LRG_SCRIPT_METHOD_END
};

static const LrgScriptMethod *
script_event_get_methods(
	LrgScriptable *scriptable,
	guint         *n_methods
){
	(void)scriptable;
	*n_methods = G_N_ELEMENTS(script_event_methods) - 1;
	return script_event_methods;
}

static void
lf_script_event_scriptable_init(LrgScriptableInterface *iface)
{
	iface->get_script_methods = script_event_get_methods;
}

/* =========================================================================
 * Script hook handlers
 * ========================================================================= */

typedef struct {
	LfScriptApi *api;       /* owned */
	gchar       *function;  /* script function to call */
	guint        id;        /* bus handler id, for self-disconnection */
	guint        failures;  /* consecutive errors */
} ScriptHandler;

static void
script_handler_free(gpointer data)
{
	ScriptHandler *handler;

	handler = (ScriptHandler *)data;
	g_object_unref(handler->api);
	g_free(handler->function);
	g_free(handler);
}

/*
 * apply_return:
 * Turns a script function's return value into the hook's result:
 * consumable hooks consume on a truthy value; decision hooks take
 * "allow"/"deny"/"no-opinion" (or true/false) as the vote; transform
 * hooks take a returned object as the new subject.
 */
static gboolean
apply_return(
	ScriptHandler *handler,
	LfHookEvent   *event,
	const GValue  *ret
){
	LfHookReduction reduction;

	reduction = lf_hook_point_get_reduction(lf_hook_event_get_point(event));
	switch (reduction) {
	case LF_HOOK_REDUCTION_CONSUMABLE:
		return value_is_truthy(ret);

	case LF_HOOK_REDUCTION_DECISION:
		if (G_VALUE_HOLDS_BOOLEAN(ret)) {
			lf_hook_event_vote(event, g_value_get_boolean(ret)
			                   ? LF_HOOK_DECISION_ALLOW : LF_HOOK_DECISION_DENY);
		} else if (value_get_string(ret) != NULL) {
			g_autoptr(GError) error = NULL;

			if (!event_vote_nick(event, value_get_string(ret), &error))
				g_message("mod %s: %s: %s", handler->api->owner,
				          handler->function, error->message);
		}
		return FALSE;

	case LF_HOOK_REDUCTION_TRANSFORM:
		if (G_VALUE_HOLDS_OBJECT(ret) && g_value_get_object(ret) != NULL)
			lf_hook_event_set_subject(event, g_value_get_object(ret));
		return FALSE;

	case LF_HOOK_REDUCTION_BROADCAST:
	default:
		return FALSE;
	}
}

/*
 * script_hook_handler:
 * Calls the script function named in @user_data with the event in the
 * backend's representation.  Script errors are reported and never
 * propagate; a handler that keeps failing is disconnected so a broken mod
 * cannot flood the log every frame.
 */
static gboolean
script_hook_handler(
	LfHookEvent *event,
	gpointer     user_data
){
	ScriptHandler *handler;
	LfScriptApi *api;
	g_autoptr(LrgScripting) scripting = NULL;
	g_autoptr(LfScriptEvent) wrapper = NULL;
	g_autoptr(GError) error = NULL;
	GValue arg = G_VALUE_INIT;
	GValue ret = G_VALUE_INIT;
	LfHookEvent *previous;
	gboolean ok;
	gboolean result;

	handler = (ScriptHandler *)user_data;
	api = handler->api;

	/* the context may be gone (mod unloaded) before its handlers are */
	if (api->scripting == NULL)
		return FALSE;
	scripting = g_object_ref(api->scripting);

	/* --- the event, as this backend can carry it --- */
	switch (api->flavor) {
	case LF_SCRIPT_FLAVOR_SCRIPTABLE:
		wrapper = (LfScriptEvent *)g_object_new(LF_TYPE_SCRIPT_EVENT, NULL);
		wrapper->event = (LfHookEvent *)g_object_ref(event);
		g_value_init(&arg, LF_TYPE_SCRIPT_EVENT);
		g_value_set_object(&arg, wrapper);
		break;
	case LF_SCRIPT_FLAVOR_NATIVE:
		g_value_init(&arg, LF_TYPE_HOOK_EVENT);
		g_value_set_object(&arg, event);
		break;
	case LF_SCRIPT_FLAVOR_SCALAR:
	default:
		g_value_init(&arg, G_TYPE_STRING);
		g_value_set_static_string(&arg,
			lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(event)));
		break;
	}

	/* --- the call, with the event published for lf.event_*() --- */
	previous = current_event;
	current_event = event;
	ok = lrg_scripting_call_function(scripting, handler->function, &ret, 1, &arg, &error);
	current_event = previous;

	if (wrapper != NULL)
		g_clear_object(&wrapper->event);
	g_value_unset(&arg);

	if (!ok) {
		handler->failures++;
		g_message("mod %s: %s handler %s failed: %s", api->owner,
		          lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(event)),
		          handler->function, error != NULL ? error->message : "unknown error");
		if (handler->failures >= LF_SCRIPT_HANDLER_MAX_FAILURES) {
			g_message("mod %s: disconnecting %s after %u consecutive failures",
			          api->owner, handler->function, handler->failures);
			/* safe while dispatching: the bus frees @handler afterwards */
			lf_hook_bus_disconnect(api->hooks, handler->id);
		}
		return FALSE;
	}
	handler->failures = 0;

	result = FALSE;
	if (G_IS_VALUE(&ret)) {
		result = apply_return(handler, event, &ret);
		g_value_unset(&ret);
	}
	return result;
}

/* remembers the last location-enter / dungeon-enter for lf.location_info() */
static gboolean
track_location(
	LfHookEvent *event,
	gpointer     user_data
){
	LfScriptApi *self;

	self = LF_SCRIPT_API(user_data);
	g_set_object(&self->last_location, event);
	return FALSE;
}

/* remembers the running game (world-ready "game") for teleport, spawn and camera */
static gboolean
track_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfScriptApi *self;
	GObject *game;

	self = LF_SCRIPT_API(user_data);
	game = lf_hook_event_get_object(event, "game");
	if (game == NULL || !LF_IS_GAME(game) || (LfGame *)game == self->game)
		return FALSE;

	if (self->game != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
	self->game = (LfGame *)game;
	g_object_add_weak_pointer(game, (gpointer *)&self->game);
	return FALSE;
}

/* =========================================================================
 * Host functions
 * ========================================================================= */

/* lf.on(hook_name, function_name [, priority]) -> handler id */
static gboolean
host_on(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	ScriptHandler *handler;
	const gchar *hook_name;
	const gchar *function;
	gint64 priority;
	guint id;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.on", n_args, 2, 3, error))
		return FALSE;
	hook_name = require_string("lf.on", args, 0, error);
	if (hook_name == NULL)
		return FALSE;
	function = require_string("lf.on", args, 1, error);
	if (function == NULL)
		return FALSE;

	priority = LF_HOOK_PRIORITY_DEFAULT;
	if (n_args == 3 && !value_get_int64(&args[2], &priority)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.on: argument 3 (priority) must be a number");
		return FALSE;
	}

	handler = g_new0(ScriptHandler, 1);
	handler->api = (LfScriptApi *)g_object_ref(self);
	handler->function = g_strdup(function);

	/* ownership of @handler passes to the bus, even on failure */
	id = lf_hook_bus_connect_by_name(self->hooks, hook_name, self->owner,
	                                 script_hook_handler, handler, script_handler_free,
	                                 (gint)CLAMP(priority, (gint64)G_MININT, (gint64)G_MAXINT),
	                                 error);
	if (id == 0)
		return FALSE;
	handler->id = id;
	g_hash_table_add(self->handler_ids, GUINT_TO_POINTER(id));

	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, (gint64)id);
	return TRUE;
}

/*
 * lf.off(id) -> true when a handler was removed.  Only ids this API's
 * lf.on() returned are accepted, so a mod cannot remove other mods' or
 * the engine's handlers by guessing ids.
 */
static gboolean
host_off(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	gint64 id;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.off", n_args, 1, 1, error))
		return FALSE;
	if (!value_get_int64(&args[0], &id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.off: argument 1 must be a handler id");
		return FALSE;
	}

	g_value_init(return_value, G_TYPE_BOOLEAN);
	if (id <= 0 || id > (gint64)G_MAXUINT ||
	    !g_hash_table_remove(self->handler_ids, GUINT_TO_POINTER((guint)id))) {
		g_value_set_boolean(return_value, FALSE);
		return TRUE;
	}
	g_value_set_boolean(return_value, lf_hook_bus_disconnect(self->hooks, (guint)id));
	return TRUE;
}

/* lf.log(message): one message line tagged with the mod id */
static gboolean
host_log(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	g_autoptr(GString) line = NULL;
	guint i;

	(void)scripting;
	(void)return_value;
	(void)error;
	self = LF_SCRIPT_API(user_data);

	/* several arguments are joined with spaces, like print() */
	line = g_string_new(NULL);
	for (i = 0; i < n_args; i++) {
		g_autofree gchar *text = NULL;

		text = value_to_text(&args[i]);
		if (i > 0)
			g_string_append_c(line, ' ');
		g_string_append(line, text != NULL ? text : "nil");
	}
	g_message("[%s] %s", self->owner, line->str);
	return TRUE;
}

/* lf.config_get(key) -> the value as YAML scalar text */
static gboolean
host_config_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *key;
	gchar *value;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.config_get", n_args, 1, 1, error))
		return FALSE;
	key = require_string("lf.config_get", args, 0, error);
	if (key == NULL)
		return FALSE;

	value = lf_config_get_value_string(self->config, key);
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "unknown option '%s'", key);
		return FALSE;
	}
	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, value);
	return TRUE;
}

/* lf.config_set(key, value) -> true; errors on unknown keys / bad values */
static gboolean
host_config_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *key;
	g_autofree gchar *text = NULL;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.config_set", n_args, 2, 2, error))
		return FALSE;
	key = require_string("lf.config_set", args, 0, error);
	if (key == NULL)
		return FALSE;

	/* numbers and booleans are accepted and spelled as YAML would */
	text = value_to_text(&args[1]);
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "lf.config_set: value for '%s' must be a string, number or boolean", key);
		return FALSE;
	}
	if (!lf_config_set_from_string(self->config, key, text, error))
		return FALSE;

	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.version() -> "0.1.0" */
static gboolean
host_version(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!check_arity("lf.version", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_static_string(return_value, lf_get_version());
	return TRUE;
}

/* lf.mod_id() -> the owner tag (mod id) */
static gboolean
host_mod_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;

	(void)scripting;
	(void)args;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.mod_id", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, self->owner);
	return TRUE;
}

/* lf.hooks() -> the LfHookBus (objects do not cross the Gjs bridge) */
static gboolean
host_hooks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!check_arity("lf.hooks", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, LF_TYPE_HOOK_BUS);
	g_value_set_object(return_value, LF_SCRIPT_API(user_data)->hooks);
	return TRUE;
}

/* lf.config() -> the LfConfig (properties readable from Lua/Python) */
static gboolean
host_config(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!check_arity("lf.config", n_args, 0, 0, error))
		return FALSE;

	g_value_init(return_value, LF_TYPE_CONFIG);
	g_value_set_object(return_value, LF_SCRIPT_API(user_data)->config);
	return TRUE;
}

/* the event of the running handler, or an error outside handlers */
static LfHookEvent *
require_current_event(
	const gchar  *name,
	GError      **error
){
	if (current_event == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: no hook event is being dispatched", name);
	return current_event;
}

/* lf.event_hook() -> the running event's hook nick */
static gboolean
host_event_hook(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!check_arity("lf.event_hook", n_args, 0, 0, error))
		return FALSE;
	event = require_current_event("lf.event_hook", error);
	if (event == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_static_string(return_value,
		lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(event)));
	return TRUE;
}

/* lf.event_get(key) -> the field's value or nil */
static gboolean
host_event_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *key;

	(void)scripting;
	(void)user_data;
	if (!check_arity("lf.event_get", n_args, 1, 1, error))
		return FALSE;
	event = require_current_event("lf.event_get", error);
	key = event != NULL ? require_string("lf.event_get", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	event_get_field(event, key, return_value);
	return TRUE;
}

/* lf.event_has(key) -> whether the field is set */
static gboolean
host_event_has(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *key;

	(void)scripting;
	(void)user_data;
	if (!check_arity("lf.event_has", n_args, 1, 1, error))
		return FALSE;
	event = require_current_event("lf.event_has", error);
	key = event != NULL ? require_string("lf.event_has", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, lf_hook_event_has_field(event, key));
	return TRUE;
}

/* lf.event_set(key [, value]) -> sets (or with no value removes) a field */
static gboolean
host_event_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *key;

	(void)scripting;
	(void)return_value;
	(void)user_data;
	if (!check_arity("lf.event_set", n_args, 1, 2, error))
		return FALSE;
	event = require_current_event("lf.event_set", error);
	key = event != NULL ? require_string("lf.event_set", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	if (n_args == 1) {
		lf_hook_event_set_string(event, key, NULL);
		return TRUE;
	}
	return event_set_field(event, key, &args[1], error);
}

/* lf.event_fields() -> "a,b,c" */
static gboolean
host_event_fields(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!check_arity("lf.event_fields", n_args, 0, 0, error))
		return FALSE;
	event = require_current_event("lf.event_fields", error);
	if (event == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, event_join_fields(event));
	return TRUE;
}

/* lf.event_vote("allow" | "deny" | "no-opinion") */
static gboolean
host_event_vote(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *nick;

	(void)scripting;
	(void)return_value;
	(void)user_data;
	if (!check_arity("lf.event_vote", n_args, 1, 1, error))
		return FALSE;
	event = require_current_event("lf.event_vote", error);
	nick = event != NULL ? require_string("lf.event_vote", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;

	return event_vote_nick(event, nick, error);
}

/*
 * lf.location_info([field]) -> a field of the last location-enter or
 * dungeon-enter event ("location-name" by default; also "region-name" and
 * "hook"), or nil before the first one.
 */
static gboolean
host_location_info(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	const gchar *field;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.location_info", n_args, 0, 1, error))
		return FALSE;

	field = "location-name";
	if (n_args == 1) {
		field = require_string("lf.location_info", args, 0, error);
		if (field == NULL)
			return FALSE;
	}
	if (self->last_location == NULL)
		return TRUE;

	if (g_strcmp0(field, "hook") == 0) {
		g_value_init(return_value, G_TYPE_STRING);
		g_value_set_static_string(return_value,
			lf_enum_to_nick(LF_TYPE_HOOK_POINT,
			                (gint)lf_hook_event_get_point(self->last_location)));
		return TRUE;
	}
	event_get_field(self->last_location, field, return_value);
	return TRUE;
}

/*
 * teleport, spawn_flat and set_camera_mode act on the running game, which
 * the API learns from world-ready.  Before that (e.g. in a mod's entry
 * point) they fail with LF_ERROR_UNSUPPORTED.
 */
static LfGame *
require_game(
	LfScriptApi  *self,
	const gchar  *name,
	GError      **error
){
	if (self->game == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s needs a running game (call it from world-ready or later)", name);
		return NULL;
	}
	return self->game;
}

/* reads a numeric argument as a double */
static gboolean
require_number(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gdouble       *out,
	GError       **error
){
	gint64 number;

	if (G_VALUE_HOLDS_DOUBLE(&args[index])) {
		*out = g_value_get_double(&args[index]);
		return TRUE;
	}
	if (G_VALUE_HOLDS_FLOAT(&args[index])) {
		*out = (gdouble)g_value_get_float(&args[index]);
		return TRUE;
	}
	if (value_get_int64(&args[index], &number)) {
		*out = (gdouble)number;
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
	            "%s: argument %u must be a number", name, index + 1);
	return FALSE;
}

/* reads arguments [first, first + 3) as an engine position */
static gboolean
require_position(
	const gchar   *name,
	const GValue  *args,
	guint          first,
	gfloat        *position,
	GError       **error
){
	guint i;
	gdouble value;

	for (i = 0; i < 3; i++) {
		if (!require_number(name, args, first + i, &value, error))
			return FALSE;
		position[i] = (gfloat)value;
	}
	return TRUE;
}

/* lf.teleport(x, y, z): moves the player's feet to an engine position */
static gboolean
host_teleport(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfGame *game;
	gfloat position[3];

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.teleport", n_args, 3, 3, error) ||
	    !require_position("lf.teleport", args, 0, position, error))
		return FALSE;
	game = require_game(self, "lf.teleport", error);
	if (game == NULL)
		return FALSE;

	lf_camera_rig_set_player_position(lf_game_get_rig(game), position);
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.spawn_flat(archive, record, x, y, z) -> flat index */
static gboolean
host_spawn_flat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfGame *game;
	LfScene *scene;
	gint64 archive;
	gint64 record;
	gfloat position[3];
	guint index;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.spawn_flat", n_args, 5, 5, error))
		return FALSE;
	if (!value_get_int64(&args[0], &archive) || archive < 0 || archive > 511 ||
	    !value_get_int64(&args[1], &record) || record < 0 || record > 255) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.spawn_flat: archive (0..511) and record (0..255) must be integers");
		return FALSE;
	}
	if (!require_position("lf.spawn_flat", args, 2, position, error))
		return FALSE;
	game = require_game(self, "lf.spawn_flat", error);
	if (game == NULL)
		return FALSE;

	scene = lf_game_get_scene(game);
	index = lf_scene_get_flat_count(scene);
	if (!lf_scene_add_flat(scene, (guint)archive, (guint)record, position, error))
		return FALSE;
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, (gint64)index);
	return TRUE;
}

/* lf.set_camera_mode("free" | "first-person" | "third-person") */
static gboolean
host_set_camera_mode(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfGame *game;
	const gchar *nick;
	gint mode;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!check_arity("lf.set_camera_mode", n_args, 1, 1, error))
		return FALSE;
	nick = require_string("lf.set_camera_mode", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_CAMERA_MODE, nick, &mode)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.set_camera_mode: unknown mode '%s' "
		            "(free, first-person, third-person)", nick);
		return FALSE;
	}
	game = require_game(self, "lf.set_camera_mode", error);
	if (game == NULL)
		return FALSE;

	lf_camera_rig_set_mode(lf_game_get_rig(game), (LfCameraMode)mode);
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, TRUE);
	return TRUE;
}

typedef struct {
	const gchar           *name;  /* flat name; "lf_" + namespace member */
	LrgScriptingCFunction  func;
} LfHostFunction;

static const LfHostFunction host_functions[] = {
	{ "lf_on", host_on },
	{ "lf_off", host_off },
	{ "lf_log", host_log },
	{ "lf_config_get", host_config_get },
	{ "lf_config_set", host_config_set },
	{ "lf_version", host_version },
	{ "lf_mod_id", host_mod_id },
	{ "lf_hooks", host_hooks },
	{ "lf_config", host_config },
	{ "lf_event_hook", host_event_hook },
	{ "lf_event_get", host_event_get },
	{ "lf_event_has", host_event_has },
	{ "lf_event_set", host_event_set },
	{ "lf_event_fields", host_event_fields },
	{ "lf_event_vote", host_event_vote },
	{ "lf_location_info", host_location_info },
	{ "lf_teleport", host_teleport },
	{ "lf_spawn_flat", host_spawn_flat },
	{ "lf_set_camera_mode", host_set_camera_mode },
	{ NULL, NULL }
};

/* =========================================================================
 * Backend detection and namespace preludes
 * ========================================================================= */

/* TRUE when @scripting is an instance of the type named @type_name */
static gboolean
scripting_is(
	LrgScripting *scripting,
	const gchar  *type_name
){
	GType type;

	/* by name, so backends absent from this build need no headers */
	type = g_type_from_name(type_name);
	return type != G_TYPE_INVALID && g_type_is_a(G_OBJECT_TYPE(scripting), type);
}

static LfScriptFlavor
detect_flavor(LrgScripting *scripting)
{
	if (LRG_IS_SCRIPTING_NATIVE(scripting))
		return LF_SCRIPT_FLAVOR_NATIVE;
	if (scripting_is(scripting, "LrgScriptingLua") ||
	    scripting_is(scripting, "LrgScriptingPython") ||
	    scripting_is(scripting, "LrgScriptingPyGObject"))
		return LF_SCRIPT_FLAVOR_SCRIPTABLE;
	return LF_SCRIPT_FLAVOR_SCALAR;
}

static LfScriptPrelude
detect_prelude(LrgScripting *scripting)
{
	if (scripting_is(scripting, "LrgScriptingLua"))
		return LF_SCRIPT_PRELUDE_LUA;
	if (scripting_is(scripting, "LrgScriptingPython") ||
	    scripting_is(scripting, "LrgScriptingPyGObject"))
		return LF_SCRIPT_PRELUDE_PYTHON;
	if (scripting_is(scripting, "LrgScriptingGjs"))
		return LF_SCRIPT_PRELUDE_JS;
	return LF_SCRIPT_PRELUDE_NONE;
}

/*
 * build_prelude:
 * Source that binds `lf` to a namespace of the flat functions, e.g.
 * `lf = { on = lf_on, ... }` in Lua.  Only constant names from the table
 * above are formatted into it.
 */
static gchar *
build_prelude(LfScriptPrelude prelude)
{
	GString *code;
	guint i;

	code = g_string_new(NULL);
	switch (prelude) {
	case LF_SCRIPT_PRELUDE_LUA:
		g_string_append(code, "lf = {");
		for (i = 0; host_functions[i].name != NULL; i++)
			g_string_append_printf(code, "%s %s = %s", i > 0 ? "," : "",
			                       host_functions[i].name + 3, host_functions[i].name);
		g_string_append(code, " }\n");
		break;
	case LF_SCRIPT_PRELUDE_PYTHON:
		g_string_append(code, "import types as _lf_types\nlf = _lf_types.SimpleNamespace(");
		for (i = 0; host_functions[i].name != NULL; i++)
			g_string_append_printf(code, "%s%s=%s", i > 0 ? ", " : "",
			                       host_functions[i].name + 3, host_functions[i].name);
		g_string_append(code, ")\ndel _lf_types\n");
		break;
	case LF_SCRIPT_PRELUDE_JS:
		/* the unit's `globalThis` parameter is the context's own scope */
		g_string_append(code, "globalThis.lf = Object.freeze({");
		for (i = 0; host_functions[i].name != NULL; i++)
			g_string_append_printf(code, "%s %s: %s", i > 0 ? "," : "",
			                       host_functions[i].name + 3, host_functions[i].name);
		g_string_append(code, " });\n");
		break;
	case LF_SCRIPT_PRELUDE_NONE:
	default:
		break;
	}
	return g_string_free(code, FALSE);
}

#ifdef LRG_HAS_GI
/*
 * add_typelib_dirs:
 * Lets GI contexts find Librefall-1.typelib (and the Graylib-1 typelib it
 * depends on) without GI_TYPELIB_PATH: the development gir directories of
 * this build, then the install location.  Done once per process.
 */
static void
add_typelib_dirs(void)
{
#if GLIB_CHECK_VERSION(2, 86, 0)
	static gsize done = 0;

	if (g_once_init_enter(&done)) {
		g_autoptr(GIRepository) repository = NULL;
		const gchar *dirs[3];
		guint i;

		/* prepending reverses the order: the last one is searched first */
		dirs[0] = LF_TYPELIBDIR;
		dirs[1] = LF_DEV_LRG_GIR_DIR;
		dirs[2] = LF_DEV_GIR_DIR;
		repository = gi_repository_dup_default();
		for (i = 0; i < G_N_ELEMENTS(dirs); i++) {
			if (g_file_test(dirs[i], G_FILE_TEST_IS_DIR))
				gi_repository_prepend_search_path(repository, dirs[i]);
		}
		g_once_init_leave(&done, 1);
	}
#endif
}

/*
 * install_gi:
 * PyGObject and Gjs see the whole engine: the Librefall-1 typelib plus
 * the `hooks` and `config` objects.  A missing typelib only limits what
 * scripts can import, so it is logged; failing to expose the objects is
 * an error (the backend's bridge is broken).
 */
static gboolean
install_gi(
	LfScriptApi     *self,
	LrgScriptingGI  *gi,
	GError         **error
){
	g_autoptr(GError) typelib_error = NULL;

	add_typelib_dirs();
	if (!lrg_scripting_gi_require_typelib(gi, "Librefall", "1", &typelib_error))
		g_message("mod %s: Librefall-1 typelib unavailable (set GI_TYPELIB_PATH): %s",
		          self->owner, typelib_error->message);

	if (!lrg_scripting_gi_expose_object(gi, "hooks", G_OBJECT(self->hooks), error))
		return FALSE;
	return lrg_scripting_gi_expose_object(gi, "config", G_OBJECT(self->config), error);
}
#endif

/* =========================================================================
 * GObject
 * ========================================================================= */

static void
lf_script_api_dispose(GObject *object)
{
	LfScriptApi *self;

	self = LF_SCRIPT_API(object);
	if (self->scripting != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->scripting), (gpointer *)&self->scripting);
		self->scripting = NULL;
	}
	g_clear_object(&self->last_location);
	if (self->game != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
		self->game = NULL;
	}

	G_OBJECT_CLASS(lf_script_api_parent_class)->dispose(object);
}

static void
lf_script_api_finalize(GObject *object)
{
	LfScriptApi *self;

	self = LF_SCRIPT_API(object);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	g_free(self->owner);
	g_hash_table_unref(self->handler_ids);

	G_OBJECT_CLASS(lf_script_api_parent_class)->finalize(object);
}

static void
lf_script_api_class_init(LfScriptApiClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_script_api_dispose;
	object_class->finalize = lf_script_api_finalize;
}

static void
lf_script_api_init(LfScriptApi *self)
{
	self->flavor = LF_SCRIPT_FLAVOR_SCALAR;
	self->game = NULL;
	self->handler_ids = g_hash_table_new(g_direct_hash, g_direct_equal);
}

/* =========================================================================
 * Public API
 * ========================================================================= */

LfScriptApi *
lf_script_api_new(
	LfHookBus   *hooks,
	LfConfig    *config,
	const gchar *owner
){
	LfScriptApi *self;

	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(owner != NULL, NULL);

	self = (LfScriptApi *)g_object_new(LF_TYPE_SCRIPT_API, NULL);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->config = (LfConfig *)g_object_ref(config);
	self->owner = g_strdup(owner);
	return self;
}

gboolean
lf_script_api_install(
	LfScriptApi  *self,
	gpointer      scripting,
	GError      **error
){
	LrgScripting *context;
	g_autofree gchar *prelude = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_SCRIPT_API(self), FALSE);
	g_return_val_if_fail(LRG_IS_SCRIPTING(scripting), FALSE);

	if (self->installed) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the script API of %s is already installed", self->owner);
		return FALSE;
	}
	context = LRG_SCRIPTING(scripting);

	/* --- ownership: the context keeps us alive, we only watch it --- */
	self->installed = TRUE;
	self->scripting = context;
	g_object_add_weak_pointer(G_OBJECT(context), (gpointer *)&self->scripting);
	g_object_set_data_full(G_OBJECT(context), "lf-script-api",
	                       g_object_ref(self), g_object_unref);
	self->flavor = detect_flavor(context);

	/* --- flat host functions, then the `lf` namespace --- */
	for (i = 0; host_functions[i].name != NULL; i++) {
		if (!lrg_scripting_register_function(context, host_functions[i].name,
		                                     host_functions[i].func, self, error))
			return FALSE;
	}

	prelude = build_prelude(detect_prelude(context));
	if (prelude[0] != '\0' &&
	    !lrg_scripting_load_string(context, "<librefall-prelude>", prelude, error))
		return FALSE;

#ifdef LRG_HAS_GI
	if (LRG_IS_SCRIPTING_GI(context) && !install_gi(self, LRG_SCRIPTING_GI(context), error))
		return FALSE;
#endif

	/* --- lf.location_info() bookkeeping, removed with the mod --- */
	lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_ENTER, self->owner,
	                         track_location, g_object_ref(self), g_object_unref,
	                         LF_HOOK_PRIORITY_EARLY);
	lf_hook_bus_connect_full(self->hooks, LF_HOOK_DUNGEON_ENTER, self->owner,
	                         track_location, g_object_ref(self), g_object_unref,
	                         LF_HOOK_PRIORITY_EARLY);
	lf_hook_bus_connect_full(self->hooks, LF_HOOK_WORLD_READY, self->owner,
	                         track_game, g_object_ref(self), g_object_unref,
	                         LF_HOOK_PRIORITY_EARLY);
	return TRUE;
}

const gchar *
lf_script_api_get_owner(LfScriptApi *self)
{
	g_return_val_if_fail(LF_IS_SCRIPT_API(self), NULL);

	return self->owner;
}

gpointer
lf_script_api_get_scripting(LfScriptApi *self)
{
	g_return_val_if_fail(LF_IS_SCRIPT_API(self), NULL);

	return self->scripting;
}

LfHookEvent *
lf_script_api_get_current_event(void)
{
	return current_event;
}
