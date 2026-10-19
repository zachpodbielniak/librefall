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
 *
 * The host functions themselves live in area modules
 * (lf-script-api-<area>.c), listed in lf-script-api-private.h; this file
 * keeps the object, the dispatch of script hook handlers, the helpers
 * the modules share and the namespace preludes.
 */

#include "librefall.h"
#include "hooks/lf-hook-event-private.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* consecutive failures after which a script handler is disconnected */
#define LF_SCRIPT_HANDLER_MAX_FAILURES (16)

G_DEFINE_FINAL_TYPE(LfScriptApi, lf_script_api, G_TYPE_OBJECT)

/* the event whose script handler is running (innermost when nested) */
static LfHookEvent *current_event = NULL;

#ifdef LRG_HAS_LUAJIT
/*
 * LF_SCRIPT_AGENT_LUA:
 * U8.7.  Inside a Lua task (lf.running() is an id), lf.agent's goal
 * calls start the goal and then wait, a frame at a time, until it ended;
 * they return whether it was done.  Outside a task they return at once.
 * lf.player.play_itself(fn[, name]) spawns fn as a task and hands it the
 * game until the player presses a key (lf-agent.h).
 */
#define LF_SCRIPT_AGENT_LUA \
	"do\n" \
	"  local agent = lf.agent\n" \
	"  local function waiting(start)\n" \
	"    return function(...)\n" \
	"      local started = start(...)\n" \
	"      if started and lf.running() ~= nil then\n" \
	"        while agent.busy() do lf.wait_frames(1) end\n" \
	"        return agent.status() == \"done\"\n" \
	"      end\n" \
	"      return started\n" \
	"    end\n" \
	"  end\n" \
	"  if agent ~= nil then\n" \
	"    for _, name in ipairs({ \"go_to\", \"goto_waypoint\", \"fight\", \"loot\", \"exit\", \"return_to_town\" }) do\n" \
	"      if agent[name] ~= nil then agent[name] = waiting(agent[name]) end\n" \
	"    end\n" \
	"  end\n" \
	"  if lf.player ~= nil and lf.player.play_itself_task ~= nil then\n" \
	"    lf.player.play_itself = function(fn, name)\n" \
	"      local id = lf.spawn(fn, name or \"play-itself\")\n" \
	"      lf.player.play_itself_task(id)\n" \
	"      return id\n" \
	"    end\n" \
	"  end\n" \
	"end\n"

/*
 * LF_SCRIPT_TASK_JIT_LUA:
 * G7.  lf.spawn turns the state's JIT off (jit.off() and a flush of the
 * compiled traces) the first time it starts a task, so the functions the
 * task calls that were defined outside it are interpreted too and the
 * scheduler's count hook reaches every loop.  The macro runtime's state
 * runs without the JIT from its creation.
 */
#define LF_SCRIPT_TASK_JIT_LUA \
	"do\n" \
	"  local spawn = lf.spawn\n" \
	"  if spawn ~= nil then\n" \
	"    lf.spawn = function(...)\n" \
	"      if jit ~= nil and jit.status() then jit.off() jit.flush() end\n" \
	"      return spawn(...)\n" \
	"    end\n" \
	"  end\n" \
	"end\n"
#endif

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
const gchar *
lf_script_value_get_string(const GValue *value)
{
	if (value == NULL || !G_VALUE_HOLDS_STRING(value))
		return NULL;
	return g_value_get_string(value);
}

/* reads any integer-like or floating value as gint64 */
gboolean
lf_script_value_get_int64(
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
 * lf_script_value_is_truthy:
 * The common ground of Lua, Python and JavaScript truthiness: false for
 * nil/None/null, FALSE, zero and the empty string; true otherwise.
 */
gboolean
lf_script_value_is_truthy(const GValue *value)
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
	if (lf_script_value_get_int64(value, &number))
		return number != 0;
	if (G_VALUE_HOLDS_OBJECT(value))
		return g_value_get_object(value) != NULL;
	if (G_VALUE_HOLDS_POINTER(value))
		return g_value_get_pointer(value) != NULL;
	return TRUE;
}

/*
 * lf_script_value_to_text:
 * Renders a scalar script value the way YAML would spell it, for
 * lf.config_set() and lf.log().  Returns NULL for non-scalars.
 */
gchar *
lf_script_value_to_text(const GValue *value)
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
	if (lf_script_value_get_int64(value, &number))
		return g_strdup_printf("%" G_GINT64_FORMAT, number);
	return NULL;
}

/* checks the argument count of a host function or method */
gboolean
lf_script_check_arity(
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
const gchar *
lf_script_require_string(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	const gchar *text;

	text = lf_script_value_get_string(&args[index]);
	if (text == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: argument %u must be a string", name, index + 1);
	return text;
}

/* copies field @key of @event into the uninitialized @out (unset if absent) */
void
lf_script_field_get(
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
 * lf_script_field_set:
 * Stores a script value as an event field: booleans, integers, numbers,
 * strings and objects keep their type; nil removes the field.
 */
gboolean
lf_script_field_set(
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
	if (lf_script_value_get_int64(value, &number)) {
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
gchar *
lf_script_fields_join(LfHookEvent *event)
{
	g_auto(GStrv) fields = NULL;

	fields = lf_hook_event_list_fields(event);
	return g_strjoinv(",", fields);
}

/* casts @text ("allow", "deny", "no-opinion") as the handler's vote */
gboolean
lf_script_vote_nick(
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
	if (!lf_script_check_arity("event:hook", n_args, 0, 0, error))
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

	if (!lf_script_check_arity("event:get", n_args, 1, 1, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	key = event != NULL ? lf_script_require_string("event:get", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	lf_script_field_get(event, key, return_value);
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

	if (!lf_script_check_arity("event:has", n_args, 1, 1, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	key = event != NULL ? lf_script_require_string("event:has", args, 0, error) : NULL;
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
	if (!lf_script_check_arity("event:fields", n_args, 0, 0, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	if (event == NULL)
		return FALSE;

	g_value_init(return_value, G_TYPE_STRING);
	g_value_take_string(return_value, lf_script_fields_join(event));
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
	if (!lf_script_check_arity("event:set", n_args, 1, 2, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	key = event != NULL ? lf_script_require_string("event:set", args, 0, error) : NULL;
	if (key == NULL)
		return FALSE;

	/* event:set(key) without a value removes the field */
	if (n_args == 1) {
		lf_hook_event_set_string(event, key, NULL);
		return TRUE;
	}
	return lf_script_field_set(event, key, &args[1], error);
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
	if (!lf_script_check_arity("event:vote", n_args, 1, 1, error))
		return FALSE;
	event = script_event_require(scriptable, error);
	nick = event != NULL ? lf_script_require_string("event:vote", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;

	return lf_script_vote_nick(event, nick, error);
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
	if (!lf_script_check_arity("event:subject", n_args, 0, 0, error))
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
	if (!lf_script_check_arity("event:set_subject", n_args, 1, 1, error))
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
		return lf_script_value_is_truthy(ret);

	case LF_HOOK_REDUCTION_DECISION:
		if (G_VALUE_HOLDS_BOOLEAN(ret)) {
			lf_hook_event_vote(event, g_value_get_boolean(ret)
			                   ? LF_HOOK_DECISION_ALLOW : LF_HOOK_DECISION_DENY);
		} else if (lf_script_value_get_string(ret) != NULL) {
			g_autoptr(GError) error = NULL;

			if (!lf_script_vote_nick(event, lf_script_value_get_string(ret), &error))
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

/*
 * track_game:
 * Remembers the running game (world-ready "game") for teleport, spawn and
 * camera, and the running session (world-ready "session", M2) for
 * lf.player, lf.world and lf.test.  Both are weak pointers.
 */
static gboolean
track_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfScriptApi *self;
	GObject *game;
	GObject *session;

	self = LF_SCRIPT_API(user_data);
	session = lf_hook_event_get_object(event, "session");
	if (session != NULL && LF_IS_SESSION(session))
		lf_script_api_set_session(self, (LfSession *)session);

	game = lf_hook_event_get_object(event, "game");
	if (game != NULL && LF_IS_GAME(game))
		lf_script_api_set_game(self, (LfGame *)game);
	return FALSE;
}

/* =========================================================================
 * Helpers shared with the area modules
 * ========================================================================= */

/* the event of the running handler, or an error outside handlers */
LfHookEvent *
lf_script_require_current_event(
	const gchar  *name,
	GError      **error
){
	if (current_event == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: no hook event is being dispatched", name);
	return current_event;
}

/*
 * teleport, spawn_flat and set_camera_mode act on the running game, which
 * the API learns from world-ready.  Before that (e.g. in a mod's entry
 * point) they fail with LF_ERROR_UNSUPPORTED.
 */
LfGame *
lf_script_api_require_game(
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

/*
 * lf.player, lf.world and lf.test act on the session, which the API learns
 * from world-ready's "session" field (or the mod host hands over for
 * --script files).  Viewer runs have no session.
 */
LfSession *
lf_script_api_require_session(
	LfScriptApi  *self,
	const gchar  *name,
	GError      **error
){
	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s needs a running game session (a new game, from world-ready or later)",
		            name);
		return NULL;
	}
	return self->session;
}

/* the session's world; a session without one (not started) is an error */
LfWorld *
lf_script_api_require_world(
	LfScriptApi  *self,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfWorld *world;

	session = lf_script_api_require_session(self, name, error);
	if (session == NULL)
		return NULL;
	world = lf_session_get_world(session);
	if (world == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: the session has no world yet", name);
	return world;
}

/* swaps the weak game pointer */
void
lf_script_api_set_game(
	LfScriptApi *self,
	LfGame      *game
){
	g_return_if_fail(LF_IS_SCRIPT_API(self));
	g_return_if_fail(game == NULL || LF_IS_GAME(game));

	if (self->game == game)
		return;
	if (self->game != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
	self->game = game;
	if (game != NULL)
		g_object_add_weak_pointer(G_OBJECT(game), (gpointer *)&self->game);
}

/* swaps the weak session pointer */
void
lf_script_api_set_session(
	LfScriptApi *self,
	LfSession   *session
){
	g_return_if_fail(LF_IS_SCRIPT_API(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (self->session == session)
		return;
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = session;
	if (session != NULL)
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);

	/* a new session starts without this script's latched input */
	memset(&self->input, 0, sizeof(self->input));
	self->walking = FALSE;
	self->jump_pending = FALSE;
}

void
lf_script_return_boolean(
	GValue   *out,
	gboolean  value
){
	g_value_init(out, G_TYPE_BOOLEAN);
	g_value_set_boolean(out, value);
}

void
lf_script_return_double(
	GValue  *out,
	gdouble  value
){
	g_value_init(out, G_TYPE_DOUBLE);
	g_value_set_double(out, value);
}

void
lf_script_return_int(
	GValue *out,
	gint64  value
){
	g_value_init(out, G_TYPE_INT64);
	g_value_set_int64(out, value);
}

void
lf_script_return_string(
	GValue      *out,
	const gchar *value
){
	if (value == NULL)
		return;
	g_value_init(out, G_TYPE_STRING);
	g_value_set_string(out, value);
}

void
lf_script_return_load_id(
	GValue  *out,
	guint64  load_id
){
	g_value_init(out, G_TYPE_STRING);
	g_value_take_string(out, g_strdup_printf("%" G_GUINT64_FORMAT, load_id));
}

/*
 * lf_script_require_load_id:
 * Load ids are 64-bit and cross the bridges as decimal strings; small
 * integers are accepted too (hand-made scenes in tests and scripts).
 */
gboolean
lf_script_require_load_id(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint64       *out,
	GError       **error
){
	const gchar *text;
	gint64 number;

	text = lf_script_value_get_string(&args[index]);
	if (text != NULL) {
		if (g_ascii_string_to_unsigned(text, 10, 1, G_MAXUINT64, out, NULL))
			return TRUE;
	} else if (!G_VALUE_HOLDS_DOUBLE(&args[index]) &&
	           lf_script_value_get_int64(&args[index], &number) && number > 0) {
		*out = (guint64)number;
		return TRUE;
	} else if (G_VALUE_HOLDS_DOUBLE(&args[index]) && g_value_get_double(&args[index]) >= 1.0 &&
	           g_value_get_double(&args[index]) < 9007199254740992.0 &&
	           g_value_get_double(&args[index]) == (gdouble)(guint64)g_value_get_double(&args[index])) {
		/* whole doubles below 2^53 are exact */
		*out = (guint64)g_value_get_double(&args[index]);
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
	            "%s: argument %u must be a load id (a decimal string)", name, index + 1);
	return FALSE;
}

/* an optional nick of @enum_type at @index; absent or nil gives @fallback */
gboolean
lf_script_optional_nick(
	const gchar   *name,
	GType          enum_type,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint           fallback,
	gint          *out,
	GError       **error
){
	const gchar *nick;

	if (index >= n_args || !G_IS_VALUE(&args[index]) ||
	    (G_VALUE_HOLDS_POINTER(&args[index]) && g_value_get_pointer(&args[index]) == NULL)) {
		*out = fallback;
		return TRUE;
	}
	nick = lf_script_value_get_string(&args[index]);
	if (nick == NULL || !lf_enum_from_nick(enum_type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: argument %u must be a %s nick", name, index + 1,
		            g_type_name(enum_type));
		return FALSE;
	}
	return TRUE;
}

/* reads a numeric argument as a double */
gboolean
lf_script_require_number(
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
	if (lf_script_value_get_int64(&args[index], &number)) {
		*out = (gdouble)number;
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
	            "%s: argument %u must be a number", name, index + 1);
	return FALSE;
}

/* reads arguments [first, first + 3) as an engine position */
gboolean
lf_script_require_position(
	const gchar   *name,
	const GValue  *args,
	guint          first,
	gfloat        *position,
	GError       **error
){
	guint i;
	gdouble value;

	for (i = 0; i < 3; i++) {
		if (!lf_script_require_number(name, args, first + i, &value, error))
			return FALSE;
		position[i] = (gfloat)value;
	}
	return TRUE;
}

/*
 * connect_script_handler:
 * Shared by lf.on() (lf-script-api-core.c): a ScriptHandler is private
 * to this file, so modules connect through this.
 */
guint
lf_script_api_connect_script_handler(
	LfScriptApi  *self,
	const gchar  *hook_name,
	const gchar  *function,
	gint          priority,
	GError      **error
){
	ScriptHandler *handler;
	guint id;

	handler = g_new0(ScriptHandler, 1);
	handler->api = (LfScriptApi *)g_object_ref(self);
	handler->function = g_strdup(function);

	/* ownership of @handler passes to the bus, even on failure */
	id = lf_hook_bus_connect_by_name(self->hooks, hook_name, self->owner,
	                                 script_hook_handler, handler, script_handler_free,
	                                 priority, error);
	if (id == 0)
		return 0;
	handler->id = id;
	g_hash_table_add(self->handler_ids, GUINT_TO_POINTER(id));
	return id;
}

/* the area modules, in registration order (lf-script-api-private.h) */
typedef struct {
	const gchar          *area;
	const LfHostFunction *functions;
} LfScriptApiModule;

#define LF_SCRIPT_API_MODULE_ENTRY(area) { #area, lf_script_api_##area##_functions },

static const LfScriptApiModule script_api_modules[] = {
	LF_SCRIPT_API_MODULES(LF_SCRIPT_API_MODULE_ENTRY)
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

/* appends one `member = flat` binding in @prelude's syntax */
static void
append_binding(
	GString         *code,
	LfScriptPrelude  prelude,
	gboolean         first,
	const gchar     *member,
	const gchar     *flat
){
	switch (prelude) {
	case LF_SCRIPT_PRELUDE_LUA:
		g_string_append_printf(code, "%s %s = %s", first ? "" : ",", member, flat);
		break;
	case LF_SCRIPT_PRELUDE_PYTHON:
		g_string_append_printf(code, "%s%s=%s", first ? "" : ", ", member, flat);
		break;
	case LF_SCRIPT_PRELUDE_JS:
		g_string_append_printf(code, "%s %s: %s", first ? "" : ",", member, flat);
		break;
	case LF_SCRIPT_PRELUDE_NONE:
	default:
		break;
	}
}

/*
 * append_nested:
 * The nested table of one area (lf.player, lf.world, lf.test): every flat
 * name "lf_<area>_<member>" of the area's module as <member>.  Members
 * are quoted so words reserved in one language (Python's `class`) still
 * work: Lua ["class"] = ..., Python **{"class": ...}, JS "class": ....
 * Lua and Python assign after the `lf` table exists; JavaScript must
 * build it inside the frozen literal, so it is emitted as a property.
 */
static void
append_nested(
	GString              *code,
	LfScriptPrelude       prelude,
	const gchar          *area,
	const LfHostFunction *functions
){
	g_autofree gchar *prefix = NULL;
	gsize prefix_len;
	gboolean first;
	guint i;

	prefix = g_strdup_printf("lf_%s_", area);
	prefix_len = strlen(prefix);
	switch (prelude) {
	case LF_SCRIPT_PRELUDE_LUA:
		g_string_append_printf(code, "lf.%s = {", area);
		break;
	case LF_SCRIPT_PRELUDE_PYTHON:
		g_string_append_printf(code, "lf.%s = _lf_types.SimpleNamespace(**{", area);
		break;
	case LF_SCRIPT_PRELUDE_JS:
		g_string_append_printf(code, ", %s: Object.freeze({", area);
		break;
	case LF_SCRIPT_PRELUDE_NONE:
	default:
		return;
	}

	first = TRUE;
	for (i = 0; functions[i].name != NULL; i++) {
		const gchar *member;

		if (!g_str_has_prefix(functions[i].name, prefix))
			continue;
		member = functions[i].name + prefix_len;
		switch (prelude) {
		case LF_SCRIPT_PRELUDE_LUA:
			g_string_append_printf(code, "%s [\"%s\"] = %s", first ? "" : ",",
			                       member, functions[i].name);
			break;
		case LF_SCRIPT_PRELUDE_PYTHON:
			g_string_append_printf(code, "%s\"%s\": %s", first ? "" : ", ",
			                       member, functions[i].name);
			break;
		case LF_SCRIPT_PRELUDE_JS:
			g_string_append_printf(code, "%s \"%s\": %s", first ? "" : ",",
			                       member, functions[i].name);
			break;
		case LF_SCRIPT_PRELUDE_NONE:
		default:
			break;
		}
		first = FALSE;
	}

	switch (prelude) {
	case LF_SCRIPT_PRELUDE_LUA:
		g_string_append(code, " }\n");
		break;
	case LF_SCRIPT_PRELUDE_PYTHON:
		g_string_append(code, "})\n");
		break;
	case LF_SCRIPT_PRELUDE_JS:
		g_string_append(code, " })");
		break;
	case LF_SCRIPT_PRELUDE_NONE:
	default:
		break;
	}
}

/* TRUE for the areas of LF_SCRIPT_API_NESTED_AREAS */
static gboolean
area_is_nested(const gchar *area)
{
	static const gchar *const nested[] = LF_SCRIPT_API_NESTED_AREAS;
	guint i;

	for (i = 0; nested[i] != NULL; i++) {
		if (g_strcmp0(nested[i], area) == 0)
			return TRUE;
	}
	return FALSE;
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

/*
 * lf_script_api_list_function_names:
 * The names build_prelude() binds: "lf_" + member flat, and the nested
 * areas' "lf.<area>.<member>".
 */
gchar **
lf_script_api_list_function_names(void)
{
	GPtrArray *names;
	guint m;
	guint i;

	names = g_ptr_array_new_with_free_func(g_free);
	for (m = 0; script_api_modules[m].area != NULL; m++) {
		const LfHostFunction *functions = script_api_modules[m].functions;
		g_autofree gchar *prefix = g_strdup_printf("lf_%s_", script_api_modules[m].area);
		gboolean nested = area_is_nested(script_api_modules[m].area);

		for (i = 0; functions[i].name != NULL; i++) {
			g_ptr_array_add(names, g_strdup_printf("lf.%s", functions[i].name + 3));
			if (nested && g_str_has_prefix(functions[i].name, prefix))
				g_ptr_array_add(names, g_strdup_printf("lf.%s.%s", script_api_modules[m].area,
				                                       functions[i].name + strlen(prefix)));
		}
	}
	g_ptr_array_sort(names, compare_names);
	/* the flat and nested tables never repeat a name, but two areas could */
	for (i = 1; i < names->len; ) {
		if (g_strcmp0(g_ptr_array_index(names, i), g_ptr_array_index(names, i - 1)) == 0)
			g_ptr_array_remove_index(names, i);
		else
			i++;
	}
	g_ptr_array_set_free_func(names, NULL);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

/*
 * build_prelude:
 * Source that binds `lf` to a namespace of the flat functions, e.g.
 * `lf = { on = lf_on, ... }` in Lua, then the nested tables of the M2
 * areas (`lf.player = { x = lf_player_x, ... }`).  Only constant names
 * from the module tables are formatted into it.
 */
static gchar *
build_prelude(LfScriptPrelude prelude)
{
	GString *code;
	gboolean first;
	guint m;
	guint i;

	code = g_string_new(NULL);
	switch (prelude) {
	case LF_SCRIPT_PRELUDE_LUA:
		g_string_append(code, "lf = {");
		break;
	case LF_SCRIPT_PRELUDE_PYTHON:
		g_string_append(code, "import types as _lf_types\nlf = _lf_types.SimpleNamespace(");
		break;
	case LF_SCRIPT_PRELUDE_JS:
		/* the unit's `globalThis` parameter is the context's own scope */
		g_string_append(code, "globalThis.lf = Object.freeze({");
		break;
	case LF_SCRIPT_PRELUDE_NONE:
	default:
		return g_string_free(code, FALSE);
	}

	/* --- every area module's functions under their flat member names --- */
	first = TRUE;
	for (m = 0; script_api_modules[m].area != NULL; m++) {
		const LfHostFunction *functions;

		functions = script_api_modules[m].functions;
		for (i = 0; functions[i].name != NULL; i++) {
			append_binding(code, prelude, first, functions[i].name + 3, functions[i].name);
			first = FALSE;
		}
	}

	/* --- JavaScript: nested areas are properties of the frozen literal --- */
	if (prelude == LF_SCRIPT_PRELUDE_JS) {
		for (m = 0; script_api_modules[m].area != NULL; m++) {
			if (area_is_nested(script_api_modules[m].area))
				append_nested(code, prelude, script_api_modules[m].area,
				              script_api_modules[m].functions);
		}
	}

	switch (prelude) {
	case LF_SCRIPT_PRELUDE_LUA:
		g_string_append(code, " }\n");
		break;
	case LF_SCRIPT_PRELUDE_PYTHON:
		g_string_append(code, ")\n");
		break;
	case LF_SCRIPT_PRELUDE_JS:
		g_string_append(code, " });\n");
		break;
	case LF_SCRIPT_PRELUDE_NONE:
	default:
		break;
	}

	/* --- Lua and Python: nested tables assigned onto `lf` --- */
	if (prelude != LF_SCRIPT_PRELUDE_JS) {
		for (m = 0; script_api_modules[m].area != NULL; m++) {
			if (area_is_nested(script_api_modules[m].area))
				append_nested(code, prelude, script_api_modules[m].area,
				              script_api_modules[m].functions);
		}
	}
	if (prelude == LF_SCRIPT_PRELUDE_PYTHON)
		g_string_append(code, "del _lf_types\n");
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
	/* G7: the options lf.config_set_scoped() changed go back at once */
	if (self->scoped_config != NULL) {
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		g_hash_table_iter_init(&iter, self->scoped_config);
		while (self->config != NULL && g_hash_table_iter_next(&iter, &key, &value)) {
			g_autoptr(GError) restore_error = NULL;

			if (!lf_config_set_from_string(self->config, (const gchar *)key, (const gchar *)value,
			                               &restore_error))
				g_warning("script %s: cannot put back %s: %s", self->owner != NULL ? self->owner : "?",
				          (const gchar *)key, restore_error->message);
		}
		g_clear_pointer(&self->scoped_config, g_hash_table_unref);
	}
	/* U8.7: "play itself" of this script ends with it */
	lf_script_api_forget_autoplay(self);
	/* M7: the quest recorder disconnects from the bus */
	g_clear_object(&self->quest_recorder);
	if (self->game != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
		self->game = NULL;
	}
	if (self->session != NULL) {
		/* U8.1: so do its save sections and their steps */
		lf_script_api_save_forget(self);
		/* M5: the effects this script registered go with it */
		if (self->owner != NULL && lf_session_get_magic(self->session) != NULL)
			lf_effect_registry_unregister_owner(
				lf_magic_get_registry(lf_session_get_magic(self->session)), self->owner);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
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
	g_free(self->fly_points);
	g_hash_table_unref(self->handler_ids);
	g_hash_table_unref(self->watch_counts);
	g_string_free(self->watch_log, TRUE);
	g_clear_pointer(&self->save_sections, g_ptr_array_unref);
	g_clear_object(&self->mod_settings);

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
	self->session = NULL;
	self->handler_ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->walk_tolerance = 0.5f;
	self->watch_counts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->watch_log = g_string_new(NULL);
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

#ifdef LRG_HAS_LUAJIT
/* the scheduler of the API's session, asked at every lf.spawn() */
static LrgScriptScheduler *
resolve_scheduler(gpointer user_data)
{
	LfScriptApi *api;
	LfMacroRunner *runner;

	api = (LfScriptApi *)g_weak_ref_get((GWeakRef *)user_data);
	if (api == NULL)
		return NULL;
	runner = api->session != NULL ? lf_macro_runner_get_for_session(api->session) : NULL;
	g_object_unref(api);
	return runner != NULL ? LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(runner)) : NULL;
}

static void
free_weak_ref(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}
#endif

gboolean
lf_script_api_install(
	LfScriptApi  *self,
	gpointer      scripting,
	GError      **error
){
	LrgScripting *context;
	g_autofree gchar *prelude = NULL;
	guint m;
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

	/* --- flat host functions of every area module, then the `lf` namespace --- */
	for (m = 0; script_api_modules[m].area != NULL; m++) {
		const LfHostFunction *functions;

		functions = script_api_modules[m].functions;
		for (i = 0; functions[i].name != NULL; i++) {
			if (!lrg_scripting_register_function(context, functions[i].name,
			                                     functions[i].func, self, error))
				return FALSE;
		}
	}

	prelude = build_prelude(detect_prelude(context));
	if (prelude[0] != '\0' &&
	    !lrg_scripting_load_string(context, "<librefall-prelude>", prelude, error))
		return FALSE;

#ifdef LRG_HAS_LUAJIT
	/* M8 (U8.3): Lua's lf.wait, lf.spawn and friends are coroutine
	 * primitives on the session's scheduler (they replace the flat ones) */
	if (LRG_IS_SCRIPTING_LUA(context)) {
		GWeakRef *ref;

		ref = g_new0(GWeakRef, 1);
		g_weak_ref_init(ref, self);
		if (!lrg_script_task_lua_install_library(LRG_SCRIPTING_LUA(context), "lf", self->owner,
		                                         resolve_scheduler, ref, free_weak_ref, error))
			return FALSE;
		/* G7: a task's own functions are interpreted (libregnum turns the JIT off for
		 * the body and the functions inside it), but a function defined outside it
		 * (a mod's top level) would run as a compiled trace, and traces skip the
		 * budget's count hook: a state that starts a task runs without the JIT from
		 * then on, so every loop a task reaches is preemptible */
		if (!lrg_scripting_load_string(context, "<librefall-task-jit>", LF_SCRIPT_TASK_JIT_LUA, error))
			return FALSE;
		/* U8.7: lf.agent's goals wait inside tasks; lf.player.play_itself(fn) */
		if (!lrg_scripting_load_string(context, "<librefall-agent>", LF_SCRIPT_AGENT_LUA, error))
			return FALSE;
	}
#endif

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

void
lf_script_api_set_mod_settings(
	LfScriptApi   *self,
	LfModSettings *settings
){
	g_return_if_fail(LF_IS_SCRIPT_API(self));
	g_return_if_fail(settings == NULL || LF_IS_MOD_SETTINGS(settings));

	g_set_object(&self->mod_settings, settings);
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
