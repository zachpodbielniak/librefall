/*
 * lf-input.c - named input actions bound from the configuration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

#include <string.h>

typedef struct {
	const gchar *name;
	gint         code;
} KeyName;

/* named keys; letters, digits, F1-F12 and KP0-KP9 are parsed */
static const KeyName key_names[] = {
	{ "Space", GRL_KEY_SPACE },
	{ "Escape", GRL_KEY_ESCAPE },
	{ "Enter", GRL_KEY_ENTER },
	{ "Return", GRL_KEY_ENTER },
	{ "Tab", GRL_KEY_TAB },
	{ "Backspace", GRL_KEY_BACKSPACE },
	{ "Insert", GRL_KEY_INSERT },
	{ "Delete", GRL_KEY_DELETE },
	{ "Right", GRL_KEY_RIGHT },
	{ "Left", GRL_KEY_LEFT },
	{ "Down", GRL_KEY_DOWN },
	{ "Up", GRL_KEY_UP },
	{ "PageUp", GRL_KEY_PAGE_UP },
	{ "PageDown", GRL_KEY_PAGE_DOWN },
	{ "Home", GRL_KEY_HOME },
	{ "End", GRL_KEY_END },
	{ "CapsLock", GRL_KEY_CAPS_LOCK },
	{ "Pause", GRL_KEY_PAUSE },
	{ "LeftShift", GRL_KEY_LEFT_SHIFT },
	{ "RightShift", GRL_KEY_RIGHT_SHIFT },
	{ "LeftControl", GRL_KEY_LEFT_CONTROL },
	{ "RightControl", GRL_KEY_RIGHT_CONTROL },
	{ "LeftAlt", GRL_KEY_LEFT_ALT },
	{ "RightAlt", GRL_KEY_RIGHT_ALT },
	{ "Apostrophe", GRL_KEY_APOSTROPHE },
	{ "Comma", GRL_KEY_COMMA },
	{ "Minus", GRL_KEY_MINUS },
	{ "Period", GRL_KEY_PERIOD },
	{ "Slash", GRL_KEY_SLASH },
	{ "Semicolon", GRL_KEY_SEMICOLON },
	{ "Equal", GRL_KEY_EQUAL },
	{ "LeftBracket", GRL_KEY_LEFT_BRACKET },
	{ "Backslash", GRL_KEY_BACKSLASH },
	{ "RightBracket", GRL_KEY_RIGHT_BRACKET },
	{ "Grave", GRL_KEY_GRAVE },
	{ "KPEnter", GRL_KEY_KP_ENTER },
	{ "KPAdd", GRL_KEY_KP_ADD },
	{ "KPSubtract", GRL_KEY_KP_SUBTRACT }
};

static const KeyName mouse_names[] = {
	{ "MouseLeft", GRL_MOUSE_BUTTON_LEFT },
	{ "MouseRight", GRL_MOUSE_BUTTON_RIGHT },
	{ "MouseMiddle", GRL_MOUSE_BUTTON_MIDDLE },
	{ "MouseSide", GRL_MOUSE_BUTTON_SIDE },
	{ "MouseExtra", GRL_MOUSE_BUTTON_EXTRA }
};

gboolean
lf_input_parse_key(
	const gchar   *name,
	LfInputDevice *device,
	gint          *code
){
	guint64 number;
	guint i;

	g_return_val_if_fail(device != NULL && code != NULL, FALSE);

	if (name == NULL || name[0] == '\0')
		return FALSE;

	*device = LF_INPUT_DEVICE_KEY;

	/* single letter or digit: raylib codes are their ASCII values */
	if (name[1] == '\0') {
		if (g_ascii_isalpha(name[0])) {
			*code = g_ascii_toupper(name[0]);
			return TRUE;
		}
		if (g_ascii_isdigit(name[0])) {
			*code = name[0];
			return TRUE;
		}
	}

	/* F1..F12 */
	if ((name[0] == 'F' || name[0] == 'f') &&
	    g_ascii_string_to_unsigned(name + 1, 10, 1, 12, &number, NULL)) {
		*code = GRL_KEY_F1 + (gint)number - 1;
		return TRUE;
	}

	/* KP0..KP9 */
	if (g_ascii_strncasecmp(name, "KP", 2) == 0 &&
	    g_ascii_string_to_unsigned(name + 2, 10, 0, 9, &number, NULL)) {
		*code = GRL_KEY_KP_0 + (gint)number;
		return TRUE;
	}

	for (i = 0; i < G_N_ELEMENTS(key_names); i++) {
		if (g_ascii_strcasecmp(name, key_names[i].name) == 0) {
			*code = key_names[i].code;
			return TRUE;
		}
	}

	for (i = 0; i < G_N_ELEMENTS(mouse_names); i++) {
		if (g_ascii_strcasecmp(name, mouse_names[i].name) == 0) {
			*device = LF_INPUT_DEVICE_MOUSE;
			*code = mouse_names[i].code;
			return TRUE;
		}
	}
	return FALSE;
}

/* lf_input_key_name: letters, digits, F and keypad keys, then the table */
gchar *
lf_input_key_name(gint code)
{
	guint i;

	if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'))
		return g_strdup_printf("%c", (gchar)code);
	if (code >= GRL_KEY_F1 && code <= GRL_KEY_F12)
		return g_strdup_printf("F%d", code - GRL_KEY_F1 + 1);
	if (code >= GRL_KEY_KP_0 && code <= GRL_KEY_KP_9)
		return g_strdup_printf("KP%d", code - GRL_KEY_KP_0);
	for (i = 0; i < G_N_ELEMENTS(key_names); i++) {
		if (key_names[i].code == code)
			return g_strdup(key_names[i].name);
	}
	return NULL;
}

typedef struct {
	LfInputDevice device;
	gint          code;
} Binding;

typedef struct {
	gchar    *name;
	GArray   *bindings;   /* Binding */
	gboolean  down;
	gboolean  pressed;    /* went down this frame and not consumed */
} Action;

/* an input held by lf_input_inject() for a number of polls */
typedef struct {
	LfInputDevice device;
	gint          code;
	guint         polls;
} Injected;

struct _LfInput {
	GObject         parent_instance;

	GArray         *injected;  /* Injected (M7) */

	LfHookBus      *hooks;
	GPtrArray      *actions;   /* Action* */
	LfInputReader   reader;
	gpointer        reader_data;
	GDestroyNotify  reader_destroy;
};

G_DEFINE_FINAL_TYPE(LfInput, lf_input, G_TYPE_OBJECT)

static void
action_free(gpointer data)
{
	Action *a;

	a = (Action *)data;
	g_free(a->name);
	g_array_unref(a->bindings);
	g_free(a);
}

static gboolean
real_reader(
	LfInputDevice device,
	gint          code,
	gpointer      user_data
){
	(void)user_data;

	if (device == LF_INPUT_DEVICE_MOUSE)
		return grl_input_is_mouse_button_down((GrlMouseButton)code);
	return grl_input_is_key_down((GrlKey)code);
}

static void
lf_input_dispose(GObject *object)
{
	LfInput *self;

	self = LF_INPUT(object);
	g_clear_object(&self->hooks);
	lf_input_set_reader(self, NULL, NULL, NULL);

	G_OBJECT_CLASS(lf_input_parent_class)->dispose(object);
}

static void
lf_input_finalize(GObject *object)
{
	g_array_unref(LF_INPUT(object)->injected);
	g_ptr_array_unref(LF_INPUT(object)->actions);
	G_OBJECT_CLASS(lf_input_parent_class)->finalize(object);
}

static void
lf_input_class_init(LfInputClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_input_dispose;
	object_class->finalize = lf_input_finalize;
}

static void
lf_input_init(LfInput *self)
{
	self->actions = g_ptr_array_new_with_free_func(action_free);
	self->injected = g_array_new(FALSE, TRUE, sizeof(Injected));
	self->reader = real_reader;
}

/*
 * resolve_bindings:
 * Parses the keys @config binds to @action into @out (cleared first).
 * Unknown key names are warned about and skipped.
 */
static void
resolve_bindings(
	LfConfig    *config,
	const gchar *action,
	GArray      *out
){
	const gchar * const *keys;
	guint k;

	g_array_set_size(out, 0);
	keys = lf_config_get_binding(config, action);
	for (k = 0; keys != NULL && keys[k] != NULL; k++) {
		Binding binding;

		if (!lf_input_parse_key(keys[k], &binding.device, &binding.code)) {
			g_warning("input: unknown key '%s' for action '%s' ignored",
			          keys[k], action);
			continue;
		}
		g_array_append_val(out, binding);
	}
}

LfInput *
lf_input_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfInput *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfInput *)g_object_new(LF_TYPE_INPUT, NULL);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;
	lf_input_reload_bindings(self, config);
	return self;
}

/*
 * lf_input_reload_bindings:
 * Every action of @config is resolved again; an action already known
 * keeps its held/pressed state (a rebind in the options window does not
 * fire a press), a new one is appended.  Actions @config no longer lists
 * keep no keys.
 */
void
lf_input_reload_bindings(
	LfInput  *self,
	LfConfig *config
){
	g_auto(GStrv) names = NULL;
	guint i;

	g_return_if_fail(LF_IS_INPUT(self));
	g_return_if_fail(LF_IS_CONFIG(config));

	/* actions the configuration dropped lose their keys */
	for (i = 0; i < self->actions->len; i++) {
		Action *known;

		known = (Action *)g_ptr_array_index(self->actions, i);
		if (lf_config_get_binding(config, known->name) == NULL)
			g_array_set_size(known->bindings, 0);
	}

	names = lf_config_list_actions(config);
	for (i = 0; names[i] != NULL; i++) {
		Action *action;
		guint j;

		action = NULL;
		for (j = 0; j < self->actions->len; j++) {
			Action *known;

			known = (Action *)g_ptr_array_index(self->actions, j);
			if (strcmp(known->name, names[i]) == 0) {
				action = known;
				break;
			}
		}
		if (action == NULL) {
			action = g_new0(Action, 1);
			action->name = g_strdup(names[i]);
			action->bindings = g_array_new(FALSE, FALSE, sizeof(Binding));
			g_ptr_array_add(self->actions, action);
		}
		resolve_bindings(config, names[i], action->bindings);
	}
}

void
lf_input_set_reader(
	LfInput        *self,
	LfInputReader   reader,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_INPUT(self));

	if (self->reader_destroy != NULL)
		self->reader_destroy(self->reader_data);

	self->reader = reader != NULL ? reader : real_reader;
	self->reader_data = user_data;
	self->reader_destroy = destroy;
}

static Action *
find_action(
	LfInput     *self,
	const gchar *name
){
	guint i;

	for (i = 0; i < self->actions->len; i++) {
		Action *a;

		a = (Action *)g_ptr_array_index(self->actions, i);
		if (g_strcmp0(a->name, name) == 0)
			return a;
	}
	return NULL;
}

void
lf_input_inject(
	LfInput       *self,
	LfInputDevice  device,
	gint           code,
	guint          polls
){
	Injected entry;
	guint i;

	g_return_if_fail(LF_IS_INPUT(self));

	polls = MAX(polls, 1u);
	for (i = 0; i < self->injected->len; i++) {
		Injected *held;

		held = &g_array_index(self->injected, Injected, i);
		if (held->device == device && held->code == code) {
			held->polls = MAX(held->polls, polls);
			return;
		}
	}
	entry.device = device;
	entry.code = code;
	entry.polls = polls;
	g_array_append_val(self->injected, entry);
}

gboolean
lf_input_inject_key(
	LfInput     *self,
	const gchar *name,
	guint        polls
){
	LfInputDevice device;
	gint code;

	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	if (!lf_input_parse_key(name, &device, &code))
		return FALSE;
	lf_input_inject(self, device, code, polls);
	return TRUE;
}

guint
lf_input_get_injected_count(LfInput *self)
{
	g_return_val_if_fail(LF_IS_INPUT(self), 0);

	return self->injected->len;
}

/* whether an injected input holds @binding down this poll */
static gboolean
injected_down(
	LfInput       *self,
	LfInputDevice  device,
	gint           code
){
	guint i;

	for (i = 0; i < self->injected->len; i++) {
		Injected *held;

		held = &g_array_index(self->injected, Injected, i);
		if (held->device == device && held->code == code)
			return TRUE;
	}
	return FALSE;
}

void
lf_input_poll(LfInput *self)
{
	guint i;

	g_return_if_fail(LF_IS_INPUT(self));

	for (i = 0; i < self->actions->len; i++) {
		Action *a;
		gboolean down;
		guint b;

		a = (Action *)g_ptr_array_index(self->actions, i);
		down = FALSE;
		for (b = 0; b < a->bindings->len && !down; b++) {
			Binding *binding;

			binding = &g_array_index(a->bindings, Binding, b);
			down = self->reader(binding->device, binding->code, self->reader_data) ||
			       injected_down(self, binding->device, binding->code);
		}

		a->pressed = FALSE;
		if (down == a->down)
			continue;

		a->down = down;
		a->pressed = down;

		/* a consumed change is invisible to the game */
		if (self->hooks != NULL &&
		    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_INPUT_ACTION) > 0) {
			g_autoptr(LfHookEvent) event = NULL;

			event = lf_hook_event_new(LF_HOOK_INPUT_ACTION);
			lf_hook_event_set_string(event, "action", a->name);
			lf_hook_event_set_boolean(event, "pressed", down);
			if (lf_hook_bus_emit(self->hooks, event))
				a->pressed = FALSE;
		}
	}

	/* injected inputs age one poll; spent ones are let go */
	for (i = self->injected->len; i > 0; i--) {
		Injected *held;

		held = &g_array_index(self->injected, Injected, i - 1u);
		if (--held->polls == 0)
			g_array_remove_index(self->injected, i - 1u);
	}
}

gboolean
lf_input_is_down(
	LfInput     *self,
	const gchar *action
){
	Action *a;

	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);

	a = find_action(self, action);
	return a != NULL && a->down;
}

gboolean
lf_input_was_pressed(
	LfInput     *self,
	const gchar *action
){
	Action *a;

	g_return_val_if_fail(LF_IS_INPUT(self), FALSE);

	a = find_action(self, action);
	return a != NULL && a->pressed;
}

guint
lf_input_get_binding_count(
	LfInput     *self,
	const gchar *action
){
	Action *a;

	g_return_val_if_fail(LF_IS_INPUT(self), 0);

	a = find_action(self, action);
	return a != NULL ? a->bindings->len : 0;
}
